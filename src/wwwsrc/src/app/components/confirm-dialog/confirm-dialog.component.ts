import { Component, ChangeDetectionStrategy, OnDestroy } from '@angular/core';
import { AlertService, ConfirmDialogData } from '../../services/alert.service';
import { ClickStopPropagation } from '../../directives/stop-propegation';
import { Subscription } from 'rxjs';

/**
 * Renders the blocking confirm dialog driven by AlertService.confirm().
 * Cancel closes the dialog immediately and invokes the cancel callback;
 * Confirm invokes the confirm callback and leaves the dialog open until the
 * caller closes it via AlertService.closeConfirm().
 */
@Component({
    selector: 'app-confirm-dialog',
    imports: [ClickStopPropagation],
    templateUrl: './confirm-dialog.component.html',
    changeDetection: ChangeDetectionStrategy.Eager,
    styleUrl: './confirm-dialog.component.css'
})
export class ConfirmDialogComponent implements OnDestroy {
    dialog: ConfirmDialogData | null = null;

    private subscription: Subscription;

    constructor(private alertService: AlertService) {
        this.subscription = this.alertService.confirmDialog$.subscribe(dialog => this.dialog = dialog);
    }

    ngOnDestroy(): void {
        this.subscription.unsubscribe();
    }

    confirm(): void {
        this.alertService.confirmConfirm();
    }

    cancel(): void {
        this.alertService.cancelConfirm();
    }
}