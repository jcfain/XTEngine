import { Component, Input, OnInit, OnDestroy, ChangeDetectionStrategy } from '@angular/core';
import { CommonModule } from '@angular/common';
import { Subscription } from 'rxjs';
import { ServerService } from '../../services/server.service';
import { WebsocketService } from '../../services/websocket.service';

interface TCodeCommand {
  name: string;
  command: string;
  hidden: boolean;
}

// Embeddable TCode command list for the players (video + external). Modeled
// on MotionProfilesComponent: a horizontal row of pill buttons that scrolls
// sideways when the commands overflow. Unlike the profiles the commands are
// momentary - clicking one sends its TCode and nothing stays toggled, exactly
// like the TCode drawer on the landing page.
@Component({
    selector: 'app-tcode-commands-panel',
    imports: [CommonModule],
    templateUrl: './tcode-commands-panel.component.html',
    // Eager like the drawer's TCodeCommandsComponent so server pushes (e.g.
    // commands edited in Settings) update the panel.
    changeDetection: ChangeDetectionStrategy.Eager,
    styleUrl: './tcode-commands-panel.component.css'
})
export class TCodeCommandsPanelComponent implements OnInit, OnDestroy {
    commands: TCodeCommand[] = [];
    // Width of the inner container, set by each usage site (same contract as
    // MotionProfilesComponent's width input).
    @Input() width: string = '50vw';

    private subscription: Subscription | undefined;

    constructor(
        private serverService: ServerService,
        private websocketService: WebsocketService
    ) {}

    // Hidden commands are filtered out here (the drawer display:none's them -
    // same visible result).
    get visibleCommands(): TCodeCommand[] {
        return this.commands.filter(cmd => !cmd.hidden);
    }

    ngOnInit(): void {
        this.subscription = this.serverService.tcodeCommands$.subscribe(commands => {
            this.commands = (commands as TCodeCommand[]) || [];
        });
    }

    ngOnDestroy(): void {
        this.subscription?.unsubscribe();
    }

    sendCommand(command: TCodeCommand): void {
        this.websocketService.sendTCode(command.command);
    }
}