#include "t_tcodefactory.h"

#include <QTest>

#include "lib/tool/tcodefactory.h"
#include "lib/lookup/tcodechannellookup.h"
#include "lib/handler/settingshandler.h"

void T_TCodeFactory::initTestCase()
{
    // Default v4 profile: Stroke is "L0" with UserMin 0 / UserMax 9999.
    TCodeChannelLookup::instance()->load(nullptr, true);
    TCodeChannelLookup::resetLiveXRange();
    // A known gamepad speed so formatTCode output is deterministic.
    SettingsHandler::setLiveGamepadSpeed(100);
}

// ---------------------------------------------------------------------------
// calculate
// ---------------------------------------------------------------------------

void T_TCodeFactory::calculateNoneAxisNoChange()
{
    TCodeFactory factory(0.0, 1.0);
    QVector<ChannelValueModel> values;
    factory.calculate(TCodeChannelLookup::None(), 0.5, values);
    QVERIFY(values.isEmpty());
}

void T_TCodeFactory::calculateAddsChannel()
{
    TCodeFactory factory(0.0, 1.0);
    QVector<ChannelValueModel> values;
    factory.calculate(TCodeChannelLookup::Stroke(), 0.5, values);

    QCOMPARE(values.size(), 1);
    QCOMPARE(values.first().Channel, TCodeChannelLookup::Stroke());
    // 0.5 in [0..1] maps to the midpoint of the live X range: (5000+9999)/2.
    QCOMPARE(values.first().Value, 7500);
}

void T_TCodeFactory::calculateFullRangeEndpoints()
{
    TCodeFactory factory(0.0, 1.0);
    QVector<ChannelValueModel> values;
    factory.calculate(TCodeChannelLookup::Stroke(), 1.0, values);
    QCOMPARE(values.first().Value, 9999);

    values.clear();
    factory.calculate(TCodeChannelLookup::Stroke(), 0.0, values);
    QCOMPARE(values.first().Value, 5000);
}

void T_TCodeFactory::calculateNegativeChannelNegates()
{
    // A negative ( "-") gamepad axis drives the lower half of the parent
    // full channel: the resulting TCode channel is the parent "L0".
    TCodeFactory factory(0.0, 1.0);
    QVector<ChannelValueModel> values;
    factory.calculate(TCodeChannelLookup::StrokeDown(), 0.5, values);

    QCOMPARE(values.size(), 1);
    QCOMPARE(values.first().Channel, TCodeChannelLookup::Stroke());
    // -0.5 in [0..1] -> qRound(5000 + 4999 * -0.5) = qRound(2500.5) = 2501
    // (qRound rounds half away from zero) - the lower half of L0.
    QCOMPARE(values.first().Value, 2501);
}

void T_TCodeFactory::calculateDoesNotDuplicate()
{
    TCodeFactory factory(0.0, 1.0);
    QVector<ChannelValueModel> values;
    factory.calculate(TCodeChannelLookup::Stroke(), 0.5, values);
    factory.calculate(TCodeChannelLookup::Stroke(), 0.6, values); // ignored

    QCOMPARE(values.size(), 1);
    QCOMPARE(values.first().Value, 7500); // the first value is kept
}

void T_TCodeFactory::calculateZeroThenNonZeroReplaces()
{
    // An axis added at 0 is removed and re-added when a non-zero value arrives.
    TCodeFactory factory(0.0, 1.0);
    QVector<ChannelValueModel> values;
    factory.calculate(TCodeChannelLookup::Stroke(), 0.0, values);
    QCOMPARE(values.size(), 1);
    QCOMPARE(values.first().Value, 5000);

    factory.calculate(TCodeChannelLookup::Stroke(), 0.5, values);
    QCOMPARE(values.size(), 1);
    QCOMPARE(values.first().Value, 7500);
}

// ---------------------------------------------------------------------------
// formatTCode
// ---------------------------------------------------------------------------

void T_TCodeFactory::formatTCodeSingleChannel()
{
    TCodeFactory factory(0.0, 1.0);
    QVector<ChannelValueModel> values = {{5000, TCodeChannelLookup::Stroke()}};
    // Padding is 4 (v4), live gamepad speed is 100.
    QCOMPARE(factory.formatTCode(&values), QString("L05000S100"));
}

void T_TCodeFactory::formatTCodePadsValue()
{
    TCodeFactory factory(0.0, 1.0);
    QVector<ChannelValueModel> values = {{5, TCodeChannelLookup::Stroke()}};
    QCOMPARE(factory.formatTCode(&values), QString("L00005S100"));
}

void T_TCodeFactory::formatTCodeClampsToMax()
{
    TCodeFactory factory(0.0, 1.0);
    QVector<ChannelValueModel> values = {{99999, TCodeChannelLookup::Stroke()}};
    QCOMPARE(factory.formatTCode(&values), QString("L09999S100"));
}

void T_TCodeFactory::formatTCodeClampsToMin()
{
    TCodeFactory factory(0.0, 1.0);
    QVector<ChannelValueModel> values = {{-5, TCodeChannelLookup::Stroke()}};
    QCOMPARE(factory.formatTCode(&values), QString("L00000S100"));
}

void T_TCodeFactory::formatTCodeMultipleChannels()
{
    TCodeFactory factory(0.0, 1.0);
    QVector<ChannelValueModel> values = {
        {5000, TCodeChannelLookup::Stroke()},
        {2500, TCodeChannelLookup::StrokeDown()}
    };
    QCOMPARE(factory.formatTCode(&values), QString("L05000S100 L0-2500S100"));
}

void T_TCodeFactory::formatTCodeSkipsEmptyChannel()
{
    TCodeFactory factory(0.0, 1.0);
    QVector<ChannelValueModel> values = {{5000, QString()}};
    QCOMPARE(factory.formatTCode(&values), QString());
}
