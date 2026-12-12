import { Component, OnInit, Output, EventEmitter, OnDestroy, ChangeDetectionStrategy } from '@angular/core';

import { FormsModule } from '@angular/forms';
import { Subscription } from 'rxjs';
import { ServerService } from '../../services/server.service';
import { WebsocketService } from '../../services/websocket.service';

// Profiles drawer content for the media toolbar (landing screen). Modeled on
// TCodeCommandsComponent: filter + close (X) header over a vertical list of
// pill buttons. Profiles are a selection - the active profile is highlighted
// and clicking one sends the same changeChannelProfile message the Motion tab
// and the players' profile panels send.
@Component({
    selector: 'app-motion-profiles-drawer',
    imports: [FormsModule],
    templateUrl: './motion-profiles-drawer.component.html',
    changeDetection: ChangeDetectionStrategy.Eager,
    styleUrl: './motion-profiles-drawer.component.css'
})
export class MotionProfilesDrawerComponent implements OnInit, OnDestroy {
  profiles: string[] = [];
  selectedProfile = '';
  filterText = '';

  // Emitted when the close (X) button is clicked so the host can collapse the
  // drawer.
  @Output() close = new EventEmitter<void>();

  private subscription: Subscription | undefined;

  // With a single profile there is nothing to select, so the hint replaces
  // the list (consistent with the player controls hiding the selector).
  get showList(): boolean {
    return this.profiles.length > 1;
  }

  get emptyMessage(): string {
    if (this.profiles.length === 0) {
      return 'No motion profiles found. Visit the settings > motion tab to add some.';
    }
    return 'Only 1 motion profile found. Visit the settings > motion tab to add more.';
  }

  get filteredProfiles(): string[] {
    const filter = this.filterText.trim().toLowerCase();
    if (!filter)
      return this.profiles;
    return this.profiles.filter(profile => profile.toLowerCase().includes(filter));
  }

  constructor(
    private websocketService: WebsocketService,
    private serverService: ServerService
  ) {}

  ngOnInit(): void {
    this.subscription = this.serverService.serverChannels$.subscribe(settings => {
      if (!settings) {
        return;
      }
      this.profiles = settings.allChannelProfileNames || [];
      this.selectedProfile = settings.selectedChannelProfile || '';
    });
  }

  ngOnDestroy(): void {
    this.subscription?.unsubscribe();
  }

  selectProfile(profile: string): void {
    if (profile === this.selectedProfile) {
      return;
    }
    this.selectedProfile = profile;
    this.websocketService.setSelectedProfile(profile);
  }
}