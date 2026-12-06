#ifndef T_XMATH_H
#define T_XMATH_H

#include <QObject>

// Unit tests for XMath: the pure math helpers used across the engine
// (range mapping, clamping, interpolation, speed, MD5, rounding).
//
// All functions are static and side-effect free except random() (bounds are
// asserted) and calculateMD5() (reads a file), so no engine state is needed.
class T_XMath : public QObject
{
    Q_OBJECT

private slots:
    // mapRange(int) - linear interpolation between two ranges.
    void mapRangeIntMidpoint();
    void mapRangeIntEndpoints();
    void mapRangeIntFullScale();
    void mapRangeIntReversedInput();

    // mapRange(qint64) - 64-bit overload.
    void mapRangeQint64();

    // mapRange(double) - double input, int output range.
    void mapRangeDouble();

    // constrain - clamps to [min, max].
    void constrainWithinRange();
    void constrainClampsLow();
    void constrainClampsHigh();

    // middle - midpoint of two values (round half away from zero).
    void middleEven();
    void middleOdd();

    // min - the smaller of two values.
    void minPicksSmaller();
    void minEqual();

    // reverseNumber - mirrors a value within [min, max].
    void reverseNumberMidpoint();
    void reverseNumberEndpoints();

    // lerp - linear interpolation with a float factor.
    void lerpEndpoints();
    void lerpMidpoint();

    // calculateSpeed - |posDiff| / timeDiff * 100, 0 for degenerate inputs.
    void calculateSpeedNormal();
    void calculateSpeedZeroPositionDiff();
    void calculateSpeedNonPositiveTimeDiff();
    void calculateSpeedAbsolutePositionDiff();

    // roundTwoDecimal / roundThreeDecimal.
    void roundTwoDecimalRounds();
    void roundThreeDecimalRounds();

    // random - bounds.
    void randomIntSingleValue();
    void randomIntWithinBounds();
    void randomQint64WithinBounds();
    void randomDoubleWithinBounds();

    // randSine - |amplitude * sin(angle)| (angle in radians), always >= 0.
    void randSineKnownAngles();
    void randSineRandomAmplitudeWithinBounds();

    // calculateMD5 - MD5 hex of a file's contents; empty for a missing file.
    void calculateMD5MatchesHash();
    void calculateMD5MissingFileIsEmpty();
};

#endif // T_XMATH_H
