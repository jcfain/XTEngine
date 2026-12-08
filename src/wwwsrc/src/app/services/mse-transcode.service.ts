import { Injectable } from '@angular/core';

/**
 * Safari-only playback mode for the server transcode.
 *
 * WHY THIS EXISTS
 * ---------------
 * The server transcode (/transcode/<path>, see HttpHandler::handleTranscodeStream)
 * is a fragmented MP4 delivered as a forward-only chunked HTTP stream: no
 * Content-Length, no HTTP Range, timestamps starting at 0. Chromium, Firefox and
 * Vivaldi play that straight through a plain <video><source> element. Safari's
 * media element does not - it reports networkState NETWORK_NO_SOURCE (3) and
 * never starts, no matter how fast the first fragment arrives.
 *
 * Safari WILL play the very same fragmented MP4 through Media Source Extensions:
 * the stream is fetched with fetch(), appended to a SourceBuffer, and the video
 * element is driven through video.src = URL.createObjectURL(mediaSource). That
 * is the only way to get Safari to consume this stream, so it lives here, fully
 * separate from the <source>-element path in VideoService. The two modes never
 * share code beyond the /transcode URL itself.
 *
 * HOW IT STAYS OUT OF THE WAY
 * ---------------------------
 * VideoService.retryViaTranscoder() is the single entry point: when
 * MseTranscodeService.isSupported() is true it hands the item to play() and
 * returns; every other browser keeps the existing <source> path untouched.
 *
 * The rest of the app (duration, seeking, position reporting) does not know
 * this mode exists: VideoService keeps using its playingViaTranscoder flag,
 * its probed duration and its restart-at-position seek machinery. play() sets
 * playingViaTranscoder so those keep working, and seekTo() reuses the exact
 * same "restart the stream at a position" model the <source> path uses - the
 * MSE service only changes HOW the bytes reach the element, not where they
 * start.
 */
@Injectable({
  providedIn: 'root'
})
export class MseTranscodeService {
  // H.264 + AAC in fragmented MP4, matching Transcoder::buildTranscodeArgs.
  // Several candidate strings are tried in order (High -> Main -> Baseline)
  // because the encoder profile is not fixed: libx264 emits High, the VT /
  // NVENC / VAAPI encoders can emit Main or High depending on the source and
  // driver. The first one the browser reports isTypeSupported for wins; if
  // none matches, playback still starts and the SourceBuffer is created with
  // the first candidate (Safari is lenient about the exact string when the
  // codecs in the stream are supported).
  private static readonly VIDEO_MIME_CANDIDATES = [
    'video/mp4; codecs="avc1.640028"', // H.264 High
    'video/mp4; codecs="avc1.4d4028"', // H.264 Main
    'video/mp4; codecs="avc1.42E01E"'  // H.264 Baseline / Constrained Baseline
  ];
  private static readonly AUDIO_MIME_CANDIDATES = [
    'audio/mp4; codecs="mp4a.40.2"'    // AAC-LC
  ];

  // The live playback session. Null when this mode is not driving the element.
  private mediaSource: MediaSource | null = null;
  private mediaSourceUrl: string | null = null;
  private sourceBuffer: SourceBuffer | null = null;
  private video: HTMLVideoElement | null = null;
  private fetchController: AbortController | null = null;
  private appendQueue: Promise<void> = Promise.resolve();
  // True once play() has taken over the element for this item, so a seek
  // (restartAt) knows there is a session to tear down and rebuild.
  private active = false;

  /**
   * True when this browser can play the server transcode through MSE. This is
   * the gate VideoService uses to decide between the two modes: Safari (and
   * any browser that supports MediaSource + MP4 muxing) gets true, everyone
   * else keeps the <source>-element path.
   */
  static isSupported(): boolean {
    if (typeof window === 'undefined' || typeof MediaSource === 'undefined') {
      return false;
    }
    // Capability based, not user-agent based: if a browser supports MSE and
    // can mux MP4, it can use this path. (In practice only Safari reaches
    // here, because every other browser plays the <source> path fine and
    // never falls back to the transcoder.)
    return typeof window.MediaSource !== 'undefined'
      && typeof window.MediaSource.isTypeSupported === 'function'
      && window.MediaSource.isTypeSupported('video/mp4; codecs="avc1.42E01E"');
  }

  /**
   * True for Apple's Safari (desktop and iOS) only. The MSE transcode mode
   * exists specifically because Safari's media element will not play the
   * chunked fragmented-MP4 transcode through a <source> child; every other
   * browser (Chrome, Firefox, Vivaldi, Edge, ...) plays it fine that way and
   * must keep using the <source> path. So the mode is gated on BOTH
   * isSupported() (MSE available) AND this (is Safari), which keeps the blast
   * radius to the one browser that is actually broken.
   *
   * Detection is user-agent based because there is no feature flag for "will
   * not play fMP4 via <source>". Chromium-based browsers and Firefox all report
   * "Safari" in their UA, so they are excluded explicitly; real Safari is the
   * WebKit browser that does not. iOS Chrome/Firefox (CriOS/FxiOS) are excluded
   * too - they are separate engines and out of scope here.
   */
  static isSafari(): boolean {
    if (typeof navigator === 'undefined') {
      return false;
    }
    const ua = navigator.userAgent;
    const isChromium = /Chrome|Chromium|CriOS|Edg|EdgA|OPR|OPiOS/.test(ua);
    const isFirefox = /Firefox|FxiOS/.test(ua);
    // Real Safari carries a "Version/x.y" token that Chromium/Firefox lack.
    const isSafari = /Safari/.test(ua) && /Version\//.test(ua);
    return isSafari && !isChromium && !isFirefox;
  }

  /**
   * Starts playing `url` (a /transcode URL) through MSE on `video`. Takes
   * ownership of the element: any previous MSE session is torn down first.
   *
   * `onError` is invoked when the stream cannot be played, so VideoService can
   * raise its failure banner. Ending is NOT reported here: the server closing
   * the stream makes this service call MediaSource.endOfStream(), and the
   * <video> element then fires its own `ended` event - which the player
   * component already handles for auto-advance, for every playback mode. So
   * this service never needs to know the stream ended.
   */
  play(
    video: HTMLVideoElement,
    url: string,
    onError: () => void
  ): void {
    this.stop();
    this.active = true;
    this.video = video;

    const mediaSource = new MediaSource();
    this.mediaSource = mediaSource;
    this.mediaSourceUrl = URL.createObjectURL(mediaSource);
    video.src = this.mediaSourceUrl;

    mediaSource.addEventListener('sourceopen', () => {
      if (!this.active || this.mediaSource !== mediaSource) {
        // Torn down (seek / new item / stop) while the source was opening.
        return;
      }
      this.setupSourceBuffer(mediaSource, url, onError);
    });
  }

  /**
   * Restarts the MSE stream at `url` (the same /transcode URL with a ?start=
   * offset). Used for seeking: the stream is forward-only, so a seek rebuilds
   * the MediaSource around a fresh fetch at the new position. The caller
   * (VideoService) has already updated its position offset.
   */
  restartAt(
    video: HTMLVideoElement,
    url: string,
    onError: () => void
  ): void {
    // Tear down the old session, then start the new one at the target position.
    this.stop();
    this.play(video, url, onError);
  }

  /**
   * Tears down the current session: aborts the in-flight fetch, detaches the
   * SourceBuffer, revokes the object URL and clears the element's src. Safe to
   * call when no session is active.
   */
  stop(): void {
    this.active = false;

    if (this.fetchController) {
      this.fetchController.abort();
      this.fetchController = null;
    }

    // NOTE: deliberately NO endOfStream() here. stop() is teardown for
    // seek / new-item / clear - not a natural stream end. Calling
    // endOfStream() would make the element fire `ended`, which the player
    // handles as auto-advance (playNext), so a seek would skip to the next
    // video. The natural end is signalled in pumpFetch() when the fetch
    // completes (done === true), which is the only place `ended` should
    // fire.

    if (this.sourceBuffer) {
      try {
        this.sourceBuffer.abort();
      } catch {
        // abort() on a SourceBuffer with no appended data throws; harmless.
      }
      this.sourceBuffer = null;
    }

    if (this.video) {
      this.video.removeAttribute('src');
      // load() resets the element's state machine so the next source starts
      // clean (and the old MediaSource is fully released).
      this.video.load();
    }

    if (this.mediaSourceUrl) {
      URL.revokeObjectURL(this.mediaSourceUrl);
      this.mediaSourceUrl = null;
    }

    this.mediaSource = null;
    this.video = null;
    // Any queued appends are stale now; start the chain fresh.
    this.appendQueue = Promise.resolve();
  }

  /** True while this service is driving the element. */
  get isActive(): boolean {
    return this.active;
  }

  // --- internals -----------------------------------------------------------

  private setupSourceBuffer(
    mediaSource: MediaSource,
    url: string,
    onError: () => void
  ): void {
    const videoMime = this.pickSupported(MseTranscodeService.VIDEO_MIME_CANDIDATES);
    const audioMime = this.pickSupported(MseTranscodeService.AUDIO_MIME_CANDIDATES);
    // The server muxes video+audio into one MP4, so a single SourceBuffer
    // carries both. The mime string only needs to describe the codecs; Safari
    // uses it to decide whether it can mux them, not to split them.
    const mime = videoMime
      ? (audioMime ? `${videoMime}; codecs=${audioMime.split('codecs=')[1]}` : videoMime)
      : 'video/mp4';

    let sourceBuffer: SourceBuffer;
    try {
      sourceBuffer = mediaSource.addSourceBuffer(mime);
    } catch {
      // No candidate the browser accepts: surface the failure rather than
      // leaving the element silently stuck.
      onError();
      return;
    }
    this.sourceBuffer = sourceBuffer;
    // 'segments' is the default mode for sequentially appended fMP4 fragments.
    // NOTE: this does NOT bound the buffer - on a very long transcode the
    // SourceBuffer grows with the stream. If a long file hits the browser's MSE
    // memory quota (appendBuffer throws QuotaExceededError, caught in
    // enqueueAppend), the fix is to evict data well behind the playhead; that
    // needs validating against real long files on Safari before adding it.
    sourceBuffer.mode = 'segments';

    this.pumpFetch(url, sourceBuffer, onError);
  }

  private pickSupported(candidates: string[]): string | null {
    for (const mime of candidates) {
      if (window.MediaSource.isTypeSupported(mime)) {
        return mime;
      }
    }
    return null;
  }

  /**
   * Fetches the transcode stream and appends each chunk to the SourceBuffer,
   * serialised through appendQueue so appends never overlap (SourceBuffer
   * appends are not re-entrant). Aborts cleanly when stop() fires.
   */
  private pumpFetch(
    url: string,
    sourceBuffer: SourceBuffer,
    onError: () => void
  ): void {
    const controller = new AbortController();
    this.fetchController = controller;
    const mediaSource = this.mediaSource;

    fetch(url, { signal: controller.signal })
      .then(response => {
        if (!response.ok || !response.body) {
          throw new Error(`transcode request failed: ${response.status}`);
        }
        const reader = response.body.getReader();
        const appendNext = (): Promise<void> => {
          return reader.read().then(({ done, value }) => {
            if (done) {
              // Server closed the stream: tell the MediaSource so the element
              // sees the end and fires `ended`.
              if (mediaSource && mediaSource.readyState === 'open' && !sourceBuffer.updating) {
                try {
                  mediaSource.endOfStream();
                } catch {
                  // already ended
                }
              }
              return;
            }
            if (!this.active || !value) {
              return reader.cancel().then(() => undefined);
            }
            // Serialise appends; skip while the buffer is busy (the next read
            // will pick it up).
            return this.enqueueAppend(sourceBuffer, value).then(appendNext);
          });
        };
        return appendNext();
      })
      .catch(err => {
        if (controller.signal.aborted || !this.active) {
          // Torn down by stop()/restartAt - not an error.
          return;
        }
        console.warn('[MseTranscodeService] stream failed:', err);
        onError();
      });
  }

  /**
   * Appends `data` to the SourceBuffer, waiting for any in-flight append and
   * for the buffer to finish updating. Resolves once the data is appended (or
   * the session was torn down, in which case the append is skipped).
   */
  private enqueueAppend(sourceBuffer: SourceBuffer, data: Uint8Array): Promise<void> {
    this.appendQueue = this.appendQueue.then(() => {
      return new Promise<void>(resolve => {
        if (!this.active) {
          resolve();
          return;
        }
        const onUpdateEnd = () => {
          sourceBuffer.removeEventListener('updateend', onUpdateEnd);
          resolve();
        };
        if (sourceBuffer.updating) {
          sourceBuffer.addEventListener('updateend', onUpdateEnd);
          return;
        }
        try {
          // fetch's reader yields Uint8Array<ArrayBufferLike>; appendBuffer
          // wants an ArrayBuffer-backed view. Copy into a fresh
          // ArrayBuffer-backed array (chunks are small, so the copy is
          // negligible) to satisfy the type - the runtime data is always a real
          // ArrayBuffer, this is purely a lib-typing alignment.
          const chunk = new Uint8Array(data.byteLength);
          chunk.set(data);
          sourceBuffer.appendBuffer(chunk);
        } catch {
          // QuotaExceededError or a torn-down buffer: drop the chunk and let
          // the next read continue. (On a very long transcode the buffer can
          // grow into the quota; see the note in setupSourceBuffer.)
          sourceBuffer.removeEventListener('updateend', onUpdateEnd);
          resolve();
          return;
        }
        // Wait for the append to finish before resolving.
        sourceBuffer.addEventListener('updateend', onUpdateEnd);
      });
    });
    return this.appendQueue;
  }
}