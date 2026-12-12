import { Component, ElementRef, EventEmitter, OnDestroy, OnInit, Output, ChangeDetectionStrategy } from '@angular/core';
import { Subscription } from 'rxjs';
import { AuthService } from '../../services/auth.service';
import { ServerService } from '../../services/server.service';
import { XrPlayerService } from '../xr-player/xr-player.service';
import { AppMenuService } from '../../services/app-menu.service';
import { VideoService } from '../../services/video.service';

/**
 * Hamburger menu for the media list toolbar. Replaces the old app header:
 * the global actions (Settings, TCode, VR Media Player, Logout) now live in a
 * compact dropdown anchored to the toolbar's left edge.
 */
@Component({
  selector: 'app-menu',
  imports: [],
  templateUrl: './app-menu.component.html',
  changeDetection: ChangeDetectionStrategy.Eager,
  styleUrl: './app-menu.component.css'
})
export class AppMenuComponent implements OnInit, OnDestroy {
  // The TCode and Profiles drawers are owned by the media toolbar (its parent),
  // so the menu just reports the click and lets the toolbar toggle the drawer.
  @Output() tcodeClick = new EventEmitter<void>();
  @Output() profilesClick = new EventEmitter<void>();

  menuOpen = false;
  xrPlayerEnabled = false;
  get logoutVisible() {
    return this.authEnabled && this.isAuthenticated;
  }
  get vrVisible() {
    return this.xrPlayerEnabled && !this.isFullScreen;
  }

  private isAuthenticated = false;
  private authEnabled: boolean | undefined = true;
  private isFullScreen = false;
  // Every service subscription is registered here so ngOnDestroy can detach
  // it. AuthService / ServerService / XrPlayerService / VideoService are
  // providedIn:'root' singletons that OUTLIVE this component; unmanaged
  // subscriptions leak and let a destroyed menu keep mutating state.
  private sub = new Subscription();

  constructor(
    private elementRef: ElementRef<HTMLElement>,
    private authService: AuthService,
    private serverService: ServerService,
    private xrService: XrPlayerService,
    private appMenuService: AppMenuService,
    private videoService: VideoService
  ) {
    this.sub.add(this.authService.isAuthenticated$.subscribe(v => {
      this.isAuthenticated = v;
    }));
    this.sub.add(this.serverService.remoteUserSettings$.subscribe(v => {
      this.authEnabled = v?.hasWebPass;
    }));
    this.sub.add(this.xrService.supported$.subscribe(v => this.xrPlayerEnabled = v));
    this.sub.add(this.videoService.isFullScreen$.subscribe(v => this.isFullScreen = v));
  }

  ngOnInit(): void {
    document.addEventListener('click', this.onDocumentClick);
  }

  ngOnDestroy(): void {
    document.removeEventListener('click', this.onDocumentClick);
    this.sub.unsubscribe();
  }

  // Close the dropdown when clicking anywhere outside of it.
  private onDocumentClick = (event: MouseEvent): void => {
    if (this.menuOpen && !this.elementRef.nativeElement.contains(event.target as Node)) {
      this.menuOpen = false;
    }
  };

  toggleMenu(): void {
    this.menuOpen = !this.menuOpen;
  }

  onSettings(): void {
    this.menuOpen = false;
    this.appMenuService.openSettings();
  }

  onVr(): void {
    this.menuOpen = false;
    this.appMenuService.openVr();
  }

  onLogout(): void {
    this.appMenuService.logout();
  }

  onTcode(): void {
    this.menuOpen = false;
    this.tcodeClick.emit();
  }

  onProfiles(): void {
    this.menuOpen = false;
    this.profilesClick.emit();
  }
}