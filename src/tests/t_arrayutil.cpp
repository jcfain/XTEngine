#include "t_arrayutil.h"

#include <QList>
#include <QTest>

#include <functional>

#include "lib/tool/array-util.h"

void T_ArrayUtil::findByValueFound()
{
    QList<int> list = {1, 2, 3, 4, 5};
    std::function<bool(const int &)> predicate = [](int value) { return value == 3; };
    int *found = ArrayUtil::FindByValue(list, predicate);
    QVERIFY(found != nullptr);
    QCOMPARE(*found, 3);
}

void T_ArrayUtil::findByValueNotFound()
{
    QList<int> list = {1, 2, 3};
    std::function<bool(const int &)> predicate = [](int value) { return value == 99; };
    int *found = ArrayUtil::FindByValue(list, predicate);
    QVERIFY(found == nullptr);
}

void T_ArrayUtil::findByValueReturnsFirstMatch()
{
    // When several elements match, the first one (in list order) is returned.
    QList<int> list = {10, 20, 30, 20};
    std::function<bool(const int &)> predicate = [](int value) { return value == 20; };
    int *found = ArrayUtil::FindByValue(list, predicate);
    QVERIFY(found != nullptr);
    QCOMPARE(*found, 20);
}
