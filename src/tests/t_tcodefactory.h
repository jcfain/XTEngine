#ifndef T_TCODEFACTORY_H
#define T_TCODEFACTORY_H

#include <QObject>

// Unit tests for TCodeFactory: converts input axis values into TCode channel
// values and formats them into TCode command strings.
//
// Depends on the TCodeChannelLookup singleton (channel model) and a few
// SettingsHandler getters (padding, live gamepad speed). The lookup is given a
// Default v4 profile and the live X range is reset so the Stroke channel maps
// deterministically (0-1 input -> 5000-9999 output).
class T_TCodeFactory : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();

    // calculate.
    void calculateNoneAxisNoChange();
    void calculateAddsChannel();
    void calculateFullRangeEndpoints();
    void calculateNegativeChannelNegates();
    void calculateDoesNotDuplicate();
    void calculateZeroThenNonZeroReplaces();

    // formatTCode.
    void formatTCodeSingleChannel();
    void formatTCodePadsValue();
    void formatTCodeClampsToMax();
    void formatTCodeClampsToMin();
    void formatTCodeMultipleChannels();
    void formatTCodeSkipsEmptyChannel();
};

#endif // T_TCODEFACTORY_H
