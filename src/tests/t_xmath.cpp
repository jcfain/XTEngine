#include "t_xmath.h"

#include <QCryptographicHash>
#include <QFile>
#include <QTemporaryDir>
#include <QTest>

#include <cmath>

#include "lib/tool/xmath.h"

// ---------------------------------------------------------------------------
// mapRange
// ---------------------------------------------------------------------------

void T_XMath::mapRangeIntMidpoint()
{
    QCOMPARE(XMath::mapRange(5, 0, 10, 0, 100), 50);
}

void T_XMath::mapRangeIntEndpoints()
{
    QCOMPARE(XMath::mapRange(0, 0, 10, 0, 100), 0);
    QCOMPARE(XMath::mapRange(10, 0, 10, 0, 100), 100);
}

void T_XMath::mapRangeIntFullScale()
{
    // Identity mapping: 0-100 -> 0-100.
    QCOMPARE(XMath::mapRange(5, 0, 100, 0, 100), 5);
    QCOMPARE(XMath::mapRange(50, 0, 100, 0, 100), 50);
    QCOMPARE(XMath::mapRange(100, 0, 100, 0, 100), 100);
}

void T_XMath::mapRangeIntReversedInput()
{
    // A reversed input range mirrors the output: 5 in [10..0] maps to 50.
    QCOMPARE(XMath::mapRange(5, 10, 0, 0, 100), 50);
}

void T_XMath::mapRangeQint64()
{
    QCOMPARE(XMath::mapRange(qint64(5), qint64(0), qint64(10), qint64(0), qint64(100)), qint64(50));
    QCOMPARE(XMath::mapRange(qint64(25), qint64(0), qint64(100), qint64(0), qint64(1000)), qint64(250));
}

void T_XMath::mapRangeDouble()
{
    QCOMPARE(XMath::mapRange(5.0, 0.0, 10.0, 0, 100), qint64(50));
    QCOMPARE(XMath::mapRange(2.5, 0.0, 10.0, 0, 100), qint64(25));
    QCOMPARE(XMath::mapRange(0.25, 0.0, 1.0, 0, 100), qint64(25));
}

// ---------------------------------------------------------------------------
// constrain
// ---------------------------------------------------------------------------

void T_XMath::constrainWithinRange()
{
    QCOMPARE(XMath::constrain(5, 0, 10), 5);
}

void T_XMath::constrainClampsLow()
{
    QCOMPARE(XMath::constrain(-5, 0, 10), 0);
}

void T_XMath::constrainClampsHigh()
{
    QCOMPARE(XMath::constrain(15, 0, 10), 10);
}

// ---------------------------------------------------------------------------
// middle / min
// ---------------------------------------------------------------------------

void T_XMath::middleEven()
{
    QCOMPARE(XMath::middle(0, 10), 5);
}

void T_XMath::middleOdd()
{
    // qRound rounds half away from zero.
    QCOMPARE(XMath::middle(0, 9), 5);
    QCOMPARE(XMath::middle(1, 2), 2);
}

void T_XMath::minPicksSmaller()
{
    QCOMPARE(XMath::min(3, 5), 3);
    QCOMPARE(XMath::min(5, 3), 3);
}

void T_XMath::minEqual()
{
    QCOMPARE(XMath::min(5, 5), 5);
}

// ---------------------------------------------------------------------------
// reverseNumber
// ---------------------------------------------------------------------------

void T_XMath::reverseNumberMidpoint()
{
    QCOMPARE(XMath::reverseNumber(3, 0, 10), 7);
}

void T_XMath::reverseNumberEndpoints()
{
    QCOMPARE(XMath::reverseNumber(0, 0, 100), 100);
    QCOMPARE(XMath::reverseNumber(100, 0, 100), 0);
}

// ---------------------------------------------------------------------------
// lerp
// ---------------------------------------------------------------------------

void T_XMath::lerpEndpoints()
{
    QCOMPARE(XMath::lerp(0, 100, 0.0f), 0);
    QCOMPARE(XMath::lerp(0, 100, 1.0f), 100);
}

void T_XMath::lerpMidpoint()
{
    QCOMPARE(XMath::lerp(0, 100, 0.5f), 50);
    QCOMPARE(XMath::lerp(10, 20, 0.5f), 15);
}

// ---------------------------------------------------------------------------
// calculateSpeed
// ---------------------------------------------------------------------------

void T_XMath::calculateSpeedNormal()
{
    // 100 positions over 1000 ms -> 10 positions per 100 ms.
    QCOMPARE(XMath::calculateSpeed(0, 0, 1000, 100), 10.0f);
}

void T_XMath::calculateSpeedZeroPositionDiff()
{
    QCOMPARE(XMath::calculateSpeed(0, 0, 1000, 0), 0.0f);
}

void T_XMath::calculateSpeedNonPositiveTimeDiff()
{
    QCOMPARE(XMath::calculateSpeed(1000, 0, 0, 100), 0.0f);
    QCOMPARE(XMath::calculateSpeed(1000, 0, 500, 100), 0.0f);
}

void T_XMath::calculateSpeedAbsolutePositionDiff()
{
    // Moving backwards is just as fast as moving forwards.
    QCOMPARE(XMath::calculateSpeed(0, 50, 1000, 150), 10.0f);
}

// ---------------------------------------------------------------------------
// rounding
// ---------------------------------------------------------------------------

void T_XMath::roundTwoDecimalRounds()
{
    QCOMPARE(XMath::roundTwoDecimal(1.234f), 1.23f);
    QCOMPARE(XMath::roundTwoDecimal(1.239f), 1.24f);
    QCOMPARE(XMath::roundTwoDecimal(0.0f), 0.0f);
}

void T_XMath::roundThreeDecimalRounds()
{
    QCOMPARE(XMath::roundThreeDecimal(1.2344f), 1.234f);
    QCOMPARE(XMath::roundThreeDecimal(1.2346f), 1.235f);
}


// ---------------------------------------------------------------------------
// random (bounds only - the value itself is non-deterministic)
// ---------------------------------------------------------------------------

void T_XMath::randomIntSingleValue()
{
    QCOMPARE(XMath::random(5, 5), 5);
}

void T_XMath::randomIntWithinBounds()
{
    for(int i = 0; i < 100; i++) {
        int value = XMath::random(1, 10);
        QVERIFY2(value >= 1 && value <= 10, qPrintable(QString("value %1 out of bounds").arg(value)));
    }
}

void T_XMath::randomQint64WithinBounds()
{
    QCOMPARE(XMath::random(qint64(0), qint64(0)), qint64(0));
    for(int i = 0; i < 100; i++) {
        qint64 value = XMath::random(qint64(1), qint64(10));
        QVERIFY2(value >= 1 && value <= 10, qPrintable(QString("value %1 out of bounds").arg(value)));
    }
}

void T_XMath::randomDoubleWithinBounds()
{
    QCOMPARE(XMath::random(0.0, 0.0), 0.0);
    for(int i = 0; i < 100; i++) {
        double value = XMath::random(1.0, 2.0);
        QVERIFY2(value >= 1.0 && value <= 2.0, qPrintable(QString("value %1 out of bounds").arg(value)));
    }
}

// ---------------------------------------------------------------------------
// randSine
// ---------------------------------------------------------------------------

void T_XMath::randSineKnownAngles()
{
    // Angle is in radians; the result is |amplitude * sin(angle)|, truncated.
    QCOMPARE(XMath::randSine(0.0, 100.0), 0);
    QCOMPARE(XMath::randSine(M_PI / 2, 100.0), 100);
    QCOMPARE(XMath::randSine(M_PI, 100.0), 0);
    QCOMPARE(XMath::randSine(3 * M_PI / 2, 100.0), 100); // negative sine is abs()'d
    // sin(M_PI/6) is 0.49999... in double precision, so 100 * that truncates
    // to 49 rather than 50.
    QCOMPARE(XMath::randSine(M_PI / 6, 100.0), 49);
}

void T_XMath::randSineRandomAmplitudeWithinBounds()
{
    // The single-argument overload picks a random amplitude in [0, 100], so
    // the result must stay within [0, 100].
    for(int i = 0; i < 100; i++) {
        int value = XMath::randSine(1.0);
        QVERIFY2(value >= 0 && value <= 100, qPrintable(QString("value %1 out of bounds").arg(value)));
    }
}

// ---------------------------------------------------------------------------
// calculateMD5
// ---------------------------------------------------------------------------

void T_XMath::calculateMD5MatchesHash()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());
    const QString path = tempDir.filePath("hash-me.txt");
    const QByteArray content = "the quick brown fox jumps over the lazy dog";
    {
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(content);
    }

    QCOMPARE(XMath::calculateMD5(path),
             QString(QCryptographicHash::hash(content, QCryptographicHash::Md5).toHex()));
}

void T_XMath::calculateMD5MissingFileIsEmpty()
{
    QVERIFY(XMath::calculateMD5("/does/not/exist.txt").isEmpty());
}
