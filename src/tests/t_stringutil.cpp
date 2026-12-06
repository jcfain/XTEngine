#include "t_stringutil.h"

#include <QTest>

#include "lib/tool/string-util.h"

void T_StringUtil::similarityIdenticalStrings()
{
    QCOMPARE(StringUtil::similarity("abc", "abc"), 1.0);
    QCOMPARE(StringUtil::similarity("the quick brown fox", "the quick brown fox"), 1.0);
}

void T_StringUtil::similarityBothEmpty()
{
    QCOMPARE(StringUtil::similarity("", ""), 1.0);
}

void T_StringUtil::similarityKnownEditDistance()
{
    // Levenshtein("kitten", "sitting") == 3, max length 7 -> (7-3)/7.
    const double expected = (7 - 3) / 7.0;
    QVERIFY(qAbs(StringUtil::similarity("kitten", "sitting") - expected) < 1e-9);
}

void T_StringUtil::similarityOneEdit()
{
    // One substitution: (3-1)/3.
    const double expected = 2.0 / 3.0;
    QVERIFY(qAbs(StringUtil::similarity("abc", "abd") - expected) < 1e-9);
}

void T_StringUtil::similarityEmptyVsNonEmpty()
{
    QCOMPARE(StringUtil::similarity("", "abc"), 0.0);
    QCOMPARE(StringUtil::similarity("abc", ""), 0.0);
}
