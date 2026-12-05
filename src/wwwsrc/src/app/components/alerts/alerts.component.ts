import { Component, ChangeDetectionStrategy, OnDestroy } from '@angular/core';
import { AlertService, AlertLevel, AlertMessage } from '../../services/alert.service';
import { Subscription } from 'rxjs';

@Component({
    selector: 'app-alerts',
    imports: [],
    templateUrl: './alerts.component.html',
    changeDetection: ChangeDetectionStrategy.Eager,
    styleUrl: './alerts.component.css'
})
export class AlertsComponent implements OnDestroy {
    readonly AlertLevel = AlertLevel;
    alerts: AlertMessage[] = [];

    private readonly levelNames: Record<AlertLevel, string> = {
        [AlertLevel.Info]: 'Info',
        [AlertLevel.Warning]: 'Warning',
        [AlertLevel.Debug]: 'Debug',
        [AlertLevel.Error]: 'Error'
    };

    private subscription: Subscription;

    constructor(private alertService: AlertService) {
        this.subscription = this.alertService.alerts$.subscribe(alerts => this.alerts = alerts);
    }

    ngOnDestroy(): void {
        this.subscription.unsubscribe();
    }

    levelName(level: AlertLevel): string {
        return this.levelNames[level];
    }

    levelClass(level: AlertLevel): string {
        return `alert-toast--${this.levelName(level).toLowerCase()}`;
    }

    dismiss(id: number): void {
        this.alertService.dismiss(id);
    }

    dismissAll(): void {
        this.alertService.dismissAll();
    }
}