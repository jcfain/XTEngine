#include "t_heatmap.h"

#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include "lib/tool/heatmap.h"
#include "lib/handler/funscripthandler.h"
#include "lib/lookup/tcodechannellookup.h"

void T_HeatMap::initTestCase()
{
    // drawSvg/getMaxHeat don't need channels, but the async MFS fallback in
    // the search path and general consistency do; give the lookup a Default
    // profile like the application starts with.
    TCodeChannelLookup::instance()->load(nullptr, true);
}

// ---------------------------------------------------------------------------
// drawSvg
// ---------------------------------------------------------------------------

void T_HeatMap::drawSvgZeroDurationIsEmpty()
{
    HeatMap heatmap;
    QHash<qint64, int> actions;
    actions[0] = 50;
    actions[1000] = 60;
    QVERIFY(heatmap.drawSvg(actions, 0).isEmpty());
}

void T_HeatMap::drawSvgEmptyActionsIsEmpty()
{
    HeatMap heatmap;
    QVERIFY(heatmap.drawSvg(QHash<qint64, int>(), 5000).isEmpty());
}

void T_HeatMap::drawSvgProducesValidSvg()
{
    HeatMap heatmap;
    QHash<qint64, int> actions;
    actions[0] = 50;
    actions[1000] = 60;
    actions[2000] = 50;

    const QString svg = heatmap.drawSvg(actions, 5000);
    QVERIFY(svg.startsWith("<svg"));
    QVERIFY(svg.endsWith("</svg>"));
    QVERIFY(svg.contains("viewBox=\"0 0 1000 40\""));
    QVERIFY(svg.contains("<path"));
}

void T_HeatMap::drawSvgSlowMovementIsGreen()
{
    // 2 positions over 10000 ms -> velocity 0.02 (green, the slowest band).
    HeatMap heatmap;
    QHash<qint64, int> actions;
    actions[0] = 50;
    actions[10000] = 52;

    const QString svg = heatmap.drawSvg(actions, 10000);
    QVERIFY(svg.contains("#00FF00"));
}

void T_HeatMap::drawSvgFastMovementIsDarkRed()
{
    // 100 positions over 100 ms -> velocity 100 (dark red, the fastest band).
    HeatMap heatmap;
    QHash<qint64, int> actions;
    actions[0] = 0;
    actions[100] = 100;

    const QString svg = heatmap.drawSvg(actions, 1000);
    QVERIFY(svg.contains("#8B0000"));
}

void T_HeatMap::drawSvgSkipsActionsBeyondDuration()
{
    // The only action is beyond the duration, so no segment is drawn and the
    // SVG contains no path element.
    HeatMap heatmap;
    QHash<qint64, int> actions;
    actions[9000] = 50;
    actions[10000] = 60;

    const QString svg = heatmap.drawSvg(actions, 5000);
    QVERIFY(!svg.isEmpty());
    QVERIFY(!svg.contains("<path"));
}

// ---------------------------------------------------------------------------
// getMaxHeat
// ---------------------------------------------------------------------------

void T_HeatMap::getMaxHeatEmptyIsZero()
{
    HeatMap heatmap;
    QCOMPARE(heatmap.getMaxHeat(QHash<qint64, int>()), qint64(0));
}

void T_HeatMap::getMaxHeatReturnsTimestamp()
{
    HeatMap heatmap;
    QHash<qint64, int> actions;
    for(qint64 i = 0; i < 100; i++)
        actions[i * 100] = (i % 2 == 0) ? 40 : 60;

    const qint64 at = heatmap.getMaxHeat(actions);
    QVERIFY(at >= 0);
}

// ---------------------------------------------------------------------------
// requestSvg / durationReported
// ---------------------------------------------------------------------------

void T_HeatMap::requestSvgWithDurationEmitsSvg()
{
    HeatMap heatmap;
    QSignalSpy spy(&heatmap, &HeatMap::svgGenerated);
    QHash<qint64, int> actions;
    actions[0] = 50;
    actions[1000] = 60;

    heatmap.requestSvg("/media/video.mp4", actions, 5000);
    QTRY_COMPARE_WITH_TIMEOUT(spy.count(), 1, 5000);
    QVERIFY(!spy.takeFirst().at(0).toString().isEmpty());
}

void T_HeatMap::requestSvgWithoutDurationHoldsPending()
{
    HeatMap heatmap;
    QSignalSpy spy(&heatmap, &HeatMap::svgGenerated);
    QHash<qint64, int> actions;
    actions[0] = 50;
    actions[1000] = 60;

    // No duration yet: the request is held pending, no signal is emitted.
    heatmap.requestSvg("/media/video.mp4", actions, 0);
    QTest::qWait(300);
    QCOMPARE(spy.count(), 0);
}

void T_HeatMap::durationReportedFlushesPending()
{
    HeatMap heatmap;
    QSignalSpy spy(&heatmap, &HeatMap::svgGenerated);
    QHash<qint64, int> actions;
    actions[0] = 50;
    actions[1000] = 60;

    heatmap.requestSvg("/media/video.mp4", actions, 0);
    heatmap.durationReported("/media/video.mp4", 5000);
    QTRY_COMPARE_WITH_TIMEOUT(spy.count(), 1, 5000);
}

void T_HeatMap::durationReportedMismatchDiscards()
{
    HeatMap heatmap;
    QSignalSpy spy(&heatmap, &HeatMap::svgGenerated);
    QHash<qint64, int> actions;
    actions[0] = 50;
    actions[1000] = 60;

    heatmap.requestSvg("/media/video.mp4", actions, 0);
    // A different file name means the pending actions are stale and discarded.
    heatmap.durationReported("/media/other.mp4", 5000);
    QTest::qWait(300);
    QCOMPARE(spy.count(), 0);
}

void T_HeatMap::durationReportedNoPendingNoSignal()
{
    HeatMap heatmap;
    QSignalSpy spy(&heatmap, &HeatMap::svgGenerated);
    // Nothing pending: reporting a duration does nothing.
    heatmap.durationReported("/media/video.mp4", 5000);
    QTest::qWait(300);
    QCOMPARE(spy.count(), 0);
}

void T_HeatMap::requestSvgEmptyActionsNoSignal()
{
    HeatMap heatmap;
    QSignalSpy spy(&heatmap, &HeatMap::svgGenerated);
    heatmap.requestSvg("/media/video.mp4", QHash<qint64, int>(), 5000);
    QTest::qWait(300);
    QCOMPARE(spy.count(), 0);
}

// ---------------------------------------------------------------------------
// drawPixmap null-paths
// ---------------------------------------------------------------------------

void T_HeatMap::drawPixmapZeroDurationIsNull()
{
    HeatMap heatmap;
    FunscriptHandler handler;
    QVERIFY(heatmap.drawPixmap(100, 40, &handler, 0).isNull());
}

void T_HeatMap::drawPixmapNoFunscriptIsNull()
{
    HeatMap heatmap;
    FunscriptHandler handler; // nothing loaded
    QVERIFY(heatmap.drawPixmap(100, 40, &handler, 5000).isNull());
}
