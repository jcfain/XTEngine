#ifndef T_HEATMAP_H
#define T_HEATMAP_H

#include <QObject>

// Unit tests for HeatMap: the funscript heat-map renderer.
//
// drawSvg and getMaxHeat are pure (no painting), so they are tested directly.
// requestSvg / durationReported drive the async svgGenerated signal and are
// tested with QSignalSpy. drawPixmap is only exercised for its null-paths
// (it paints into a QPixmap, which needs a GUI app this suite does not use).
class T_HeatMap : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();

    // drawSvg.
    void drawSvgZeroDurationIsEmpty();
    void drawSvgEmptyActionsIsEmpty();
    void drawSvgProducesValidSvg();
    void drawSvgSlowMovementIsGreen();
    void drawSvgFastMovementIsDarkRed();
    void drawSvgSkipsActionsBeyondDuration();

    // getMaxHeat.
    void getMaxHeatEmptyIsZero();
    void getMaxHeatReturnsTimestamp();

    // requestSvg / durationReported (async svgGenerated signal).
    void requestSvgWithDurationEmitsSvg();
    void requestSvgWithoutDurationHoldsPending();
    void durationReportedFlushesPending();
    void durationReportedMismatchDiscards();
    void durationReportedNoPendingNoSignal();
    void requestSvgEmptyActionsNoSignal();

    // drawPixmap null-paths.
    void drawPixmapZeroDurationIsNull();
    void drawPixmapNoFunscriptIsNull();
};

#endif // T_HEATMAP_H
